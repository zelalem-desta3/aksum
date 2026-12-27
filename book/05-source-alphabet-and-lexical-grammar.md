# Chapter 5 — The Source Alphabet, Unicode, and Lexical Grammar

**Edition basis:** AKSUM 3.0.1 C11 compiler source in this repository.

**Evidence boundary:** This chapter describes behavior visible in c-compiler/src/token.c, c-compiler/src/lexer.c, c-compiler/src/utf8.c, and their public headers. A token being recognized by the lexer does not prove that every parser context accepts it. The complete programs in book/examples are checked, built, and executed by the dedicated book workflow. Other syntax fragments are source-derived; run them with the release compiler before treating them as conformance tests.

A programming language is not defined by what its author intended a character to mean. It is defined by what the implementation accepts, how it classifies the input, and what later compiler stages do with the resulting tokens. AKSUM's lexer is Unicode-aware: it reads UTF-8, validates it, normalizes a limited set of canonical combinations, classifies code points, and emits tokens carrying source positions.

## 5.1 From bytes to tokens

A source file is stored as bytes. AKSUM source is expected to be UTF-8. A visible Ge'ez syllable is not one byte: a code point in the Ethiopic block normally occupies three bytes in UTF-8. The compiler must not advance through source by assuming one byte equals one displayed character.

The frontend performs these operations in this order:

1. Validate the raw byte sequence as strict UTF-8.
2. Reject malformed sequences and the replacement character U+FFFD.
3. Normalize the validated text through the compiler's NFC routine.
4. Scan Unicode code points, tracking line and column.
5. Recognize whitespace, comments, identifiers, keywords, numbers, strings, character literals, lifetimes, operators, and punctuation.
6. Append an explicit end-of-file token.

The public interfaces are declared in c-compiler/include/utf8.h and c-compiler/include/lexer.h. The implementation is in c-compiler/src/utf8.c and c-compiler/src/lexer.c.

A token stores more than its spelling. The Token structure in token.h records:

| Field | Meaning |
|---|---|
| type | Token category, such as TOKEN_KW_FUNC or TOKEN_INTEGER. |
| lexeme | Source spelling retained for diagnostics and dumps. |
| length | Lexeme length in bytes, not displayed glyphs. |
| line, column | One-based source location maintained by the scanner. |
| position | Byte offset in the normalized source buffer. |
| int_value, float_value | Parsed numeric value when applicable. |
| string_value | Decoded string/character content or lifetime name, depending on token. |
| bool_value | Boolean payload for true/false keyword tokens. |
| is_geez_keyword | True when the spelling came from the Ge'ez keyword table. |
| num_suffix | Explicit numeric suffix classification. |

The distinction between length and column matters. A UTF-8 Ge'ez token can occupy several bytes while advancing the displayed source column by one code point. Combining marks are treated specially by the column counter.

## 5.2 UTF-8 validity: what is accepted and rejected

The strict decoder utf8_decode_strict accepts one-, two-, three-, and four-byte UTF-8 encodings only when they encode a valid Unicode scalar value. It rejects:

- A continuation byte in a position where a leading byte is required.
- A truncated multi-byte sequence.
- An overlong encoding (a code point encoded using more bytes than necessary).
- UTF-16 surrogate values U+D800 through U+DFFF.
- Values above U+10FFFF.
- A decoded U+FFFD replacement character in source input.

Invalid input produces a diagnostic at the UTF-8 validation stage. The compiler does not silently continue by treating arbitrary invalid bytes as Ge'ez letters.

**Practical rule:** save every .ኣክ file as UTF-8. In editors, choose UTF-8 explicitly and avoid legacy encodings. If a source file was copied through a system that changes encoding, validate it before debugging language syntax.

### Unicode normalization: a carefully limited claim

The frontend calls a routine named utf8_normalize_nfc. It strips a UTF-8 byte-order mark at the start of the file and composes a table of common Latin base-letter plus combining-mark pairs. The source currently shows a finite in-project composition table; it is not a call to a complete system Unicode normalization library.

Therefore, do not infer that the compiler implements every normalization mapping in the Unicode Standard simply because the function is named NFC. The book should describe the actual table and tests for each release. For ordinary Ge'ez source, use the normal precomposed Ethiopic characters supplied by a trusted keyboard or editor, and avoid manually constructing unusual combining sequences in identifiers.

## 5.3 The Ge'ez and Latin identifier alphabet

The UTF-8 classifier currently recognizes these identifier-start classes:

- Ge'ez/Ethiopic letters in U+1200–U+135C.
- Additional Ethiopic-related ranges U+1380–U+138F, U+2D80–U+2DDF, and U+AB00–U+AB2F.
- ASCII letters A–Z and a–z.
- Underscore _.
- A limited Latin-1/Latin Extended range U+00C0–U+02AF, excluding multiplication sign U+00D7 and division sign U+00F7.

Identifier continuation additionally permits ASCII decimal digits and recognized combining marks. The scanner does not classify every Unicode letter in every writing system as an identifier-start character. Do not promise universal Unicode identifier support.

Examples of identifier spellings that follow the visible classifier include:

~~~aksum
main
total
_total
ተማሪ
ውጤት
~~~

The keyword lookup is exact and case-sensitive. For example, func is a keyword, while Func is not the same spelling and is scanned as an identifier. A Ge'ez keyword must match the exact UTF-8 spelling in the table.

## 5.4 Whitespace and the Ethiopic wordspace

The scanner skips the following whitespace code points:

| Character | Code point | Meaning |
|---|---:|---|
| ordinary space | U+0020 | ASCII space |
| horizontal tab | U+0009 | Tab |
| carriage return | U+000D | CR |
| line feed | U+000A | LF; advances to the next source line |
| ፡ | U+1361 | Ethiopic wordspace |

The Ethiopic wordspace is lexical whitespace. It separates tokens; it is not a statement terminator and does not replace a comma, colon, semicolon, or brace.

Example (spacing is illustrative; this fragment is not a complete program):

~~~aksum
ተግባር፡ add(a: i64, b: i64) -> i64 {
    ተመለስ a + b;
}
~~~

The scanner also accepts ordinary ASCII spaces and tabs in the same source file.

## 5.5 Comments

Two comment forms are implemented.

### Line comment: //

A pair of consecutive forward slashes starts a comment that continues up to, but does not consume, the line-feed code point.

~~~aksum
// This line is ignored by the lexer.
ተግባር main(): int {
    ተመለስ 0; // The comment begins after the semicolon.
}
~~~

### Block comment: /* ... */

A slash followed by an asterisk begins a block comment. The scanner searches for the next asterisk followed by a slash. If the closing pair is missing, it emits an unterminated-block-comment diagnostic at the opening location.

~~~aksum
/*
  A block comment can span lines.
  Ge'ez text inside it is not tokenized.
*/
~~~

The scanner implementation does not show nested block-comment depth tracking. Consequently, do not teach nested block comments as supported syntax. The first closing */ ends the block comment.

A documentation-looking prefix such as /// is lexically just a line comment in this scanner. Whether a separate documentation generator interprets such comments is a later tool behavior and must be documented from that tool's implementation, not guessed from the lexer.

## 5.6 Complete keyword inventory in the C11 lexer

The keyword table in c-compiler/src/token.c maps the following spellings. The English and Ge'ez spellings in each row produce the same token category.

| Token category | English spelling(s) | Ge'ez spelling | Meaning |
|---|---|---|---|
| TOKEN_KW_IF | if | ከሆነ | Conditional branch |
| TOKEN_KW_ELSE | else | ሌላ | Alternative branch |
| TOKEN_KW_FOR | for | ለ | For-loop construct |
| TOKEN_KW_WHILE | while | እስከ | While-loop construct |
| TOKEN_KW_RETURN | return | ተመለስ | Return from a function |
| TOKEN_KW_FUNC | func, fn | ተግባር | Function declaration/type construct |
| TOKEN_KW_STRUCT | struct | መዋቅር | Structure declaration |
| TOKEN_KW_VAR | var, let | ለውጥ | Mutable binding declaration |
| TOKEN_KW_CONST | const | ቋሚ | Constant declaration |
| TOKEN_KW_TYPE | type | አይነት | Type declaration |
| TOKEN_KW_ENUM | enum | መረጃ | Enumeration declaration |
| TOKEN_KW_UNION | union | ጥምረት | Union declaration |
| TOKEN_KW_BREAK | break | ሰብስብ | Leave a loop/switch construct |
| TOKEN_KW_CONTINUE | continue | ቀጥል | Continue the next loop iteration |
| TOKEN_KW_SWITCH | switch | ወደ | Switch construct |
| TOKEN_KW_CASE | case | ጉዳይ | Switch case |
| TOKEN_KW_DEFAULT | default | ነባሪ | Default switch branch |
| TOKEN_KW_TRUE | true | እውነት | Boolean true |
| TOKEN_KW_FALSE | false | ሐሰት | Boolean false |
| TOKEN_KW_VOID | void | ባዶ | Void type |
| TOKEN_KW_DEFER | defer | አስተናግድ | Deferred statement |
| TOKEN_KW_IMPORT | import | ጨምር | Import declaration |
| TOKEN_KW_IN | in | ውስጥ | Membership/iteration keyword |

There are 23 token categories in this table. There are 25 English spellings because func/fn and var/let are aliases. The C11 lexer table has one Ge'ez spelling per category.

**Do not add a Ge'ez keyword because it appears in an older language document.** The 3.0.1 C11 token table is the evidence for the spellings above. Other words in the grammar may be contextual identifiers consumed by the parser rather than reserved lexer keywords.

### Keyword examples

The following examples show the token vocabulary in context. They are teaching fragments, not separate complete programs.

~~~aksum
ተግባር calculate(): i64 {
    ለውጥ result: i64 = 40 + 2;
    ተመለስ result;
}
~~~

~~~aksum
ከሆነ (ready) {
    // true branch
} ሌላ {
    // alternative branch
}
~~~

~~~aksum
ቋሚ answer: i64 = 42;
~~~

The parser, not the keyword table alone, determines whether a fragment is a legal declaration or statement in its surrounding context.

## 5.7 Integer literals

The scanner recognizes decimal integers, hexadecimal integers, binary integers, and Ethiopic numeral sequences.

### Decimal

A decimal integer begins with an ASCII digit and continues through ASCII digits and underscores.

~~~aksum
42
1_000
2026
~~~

Underscores are removed before conversion to the internal numeric value. Use separators only between digit groups.

### Hexadecimal

A hexadecimal integer begins with 0x or 0X, followed by hexadecimal digits and underscores.

~~~aksum
0x2A
0xFF00
0xCA_FE
~~~

### Binary

A binary integer begins with 0b or 0B, followed by 0, 1, and underscores.

~~~aksum
0b101010
0b1111_0000
~~~

### Ethiopic numerals

The scanner recognizes code points U+1369 through U+137C as Ethiopic numeral characters. It collects a consecutive numeral sequence and passes it to utf8_parse_ethiopic_numeral_checked. Invalid sequences and 64-bit overflow produce diagnostics.

~~~aksum
፲፭
፵፪
~~~

The exact value of an Ethiopic numeral sequence is determined by the numeral parser, not by treating each glyph as an independent decimal digit. The compiler's checked parser is the authoritative definition of valid ordering and value. Consult the numeral test cases in c-compiler/tests/test_compiler.c when investigating a disputed sequence.

### Numeric suffixes

The lexer recognizes these suffix spellings:

| Suffix | Category | Numeric family |
|---|---|---|
| i8 | TOK_SUFFIX_I8 | signed 8-bit |
| u8 | TOK_SUFFIX_U8 | unsigned 8-bit |
| i16 | TOK_SUFFIX_I16 | signed 16-bit |
| u16 | TOK_SUFFIX_U16 | unsigned 16-bit |
| i32 | TOK_SUFFIX_I32 | signed 32-bit |
| u32 | TOK_SUFFIX_U32 | unsigned 32-bit |
| i64 | TOK_SUFFIX_I64 | signed 64-bit |
| u64 | TOK_SUFFIX_U64 | unsigned 64-bit |
| f32 | TOK_SUFFIX_F32 | 32-bit float |
| f64 | TOK_SUFFIX_F64 | 64-bit float |

The suffix scanner only attaches a suffix when the following byte does not continue an identifier. Suffix recognition is lexical; semantic range checking and type conversion are later responsibilities.

## 5.8 Floating-point literals

A decimal floating literal is recognized when a decimal digit sequence is followed by a dot that is not the beginning of a range operator and then by at least one decimal digit. Thus the scanner's decimal form requires digits on both sides of the decimal point.

~~~aksum
3.14
0.5
12.0
~~~

A number such as 7. is not recognized by this scanner as a floating-point token using that rule. The dot is scanned separately. The scanner code shown does not implement exponent notation in the decimal-number branch; do not publish 1.0e-5 as a supported literal unless a later implementation or test proves it.

The f32 and f64 suffixes can cause a scanned decimal number to be classified as a float. The lexer converts the cleaned decimal spelling with strtod; type semantics are applied after tokenization.

## 5.9 String literals and escapes

A string begins and ends with a double quote. The lexer stores the original source lexeme and a decoded string payload.

The escape cases explicitly handled by the scanner are:

| Source escape | Stored character |
|---|---|
| \n | line feed |
| \t | horizontal tab |
| \r | carriage return |
| \0 | NUL byte |
| \" | double quote |
| \\ | backslash |
| \xHH | byte represented by two hexadecimal digits |

A string that reaches end-of-file before a closing double quote produces an unterminated-string diagnostic.

~~~aksum
"ሰላም"
"line one\nline two"
"quote: \""
"backslash: \\"
~~~

The \xHH escape is a byte escape. Do not assume that an arbitrary byte value produced by it is necessarily a valid UTF-8 character. The scanner code should be consulted for exact behavior of unknown escape letters. This chapter does not promise C-compatible octal escapes, Unicode \u escapes, raw strings, interpolation, or multiline-string syntax.

## 5.10 Character literals and lifetime tokens

The single quote has two scanner roles.

A character literal uses a single quoted character:

~~~aksum
'A'
'ሀ'
'\n'
'\t'
'\\'
'\''
~~~

The scanner copies the UTF-8 bytes for an ordinary character into a small local buffer. A character literal is not the same thing as a one-byte ASCII integer; its type and interpretation are handled by later compiler stages.

A lifetime token begins with a single quote followed by an ASCII letter or underscore, and may continue with ASCII letters, digits, or underscores:

~~~aksum
'a
'static
'buffer
~~~

The lexer emits TOKEN_LIFETIME and stores the lifetime name without the leading quote in its auxiliary string value. A one-letter name immediately followed by a closing quote is recognized as a character literal rather than a lifetime. Lifetime syntax is ASCII-only in the scanner shown here; do not use Ge'ez characters in lifetime names unless the lexer changes.

## 5.11 Operators: every spelling emitted by the scanner

The scanner checks multi-character operators before single-character operators. This ordering is essential: == must become one equality token rather than two assignment tokens, and ... must be recognized before the shorter dot forms.

### Arithmetic and compound assignment

| Spelling | Token | Typical role |
|---|---|---|
| = | TOKEN_EQUAL | Assignment and initializer separator |
| + | TOKEN_PLUS | Addition / unary plus where grammar permits |
| - | TOKEN_MINUS | Subtraction / unary minus |
| * | TOKEN_STAR | Multiplication / pointer type marker in type grammar |
| / | TOKEN_SLASH | Division |
| % | TOKEN_PERCENT | Remainder |
| += | TOKEN_PLUS_EQUAL | Add and assign |
| -= | TOKEN_MINUS_EQUAL | Subtract and assign |
| *= | TOKEN_STAR_EQUAL | Multiply and assign |
| /= | TOKEN_SLASH_EQUAL | Divide and assign |
| %= | TOKEN_PERCENT_EQUAL | Remainder and assign |

The lexer recognizes %= as a token, but the assignment parser branch inspected for this edition handles =, +=, -=, *=, and /=; it does not include %= as a compound-assignment statement. Lexical recognition is not sufficient to claim grammar support.

### Comparison and logical operators

| Spelling | Token | Typical role |
|---|---|---|
| < | TOKEN_LESS | Less than / generic delimiter in parser contexts |
| > | TOKEN_GREATER | Greater than / generic delimiter |
| <= | TOKEN_LESS_EQUAL | Less than or equal |
| >= | TOKEN_GREATER_EQUAL | Greater than or equal |
| == | TOKEN_EQUAL_EQUAL | Equality |
| != | TOKEN_BANG_EQUAL | Inequality |
| && | TOKEN_LOGICAL_AND | Logical conjunction |
| \|\| | TOKEN_LOGICAL_OR | Logical disjunction |
| ! | TOKEN_BANG | Logical negation in expression grammar |

### Bitwise and shift operators

| Spelling | Token | Typical role |
|---|---|---|
| & | TOKEN_AMPERSAND | Bitwise AND / reference marker in type grammar |
| \| | TOKEN_PIPE | Bitwise OR / pattern or type grammar where supported |
| ^ | TOKEN_CARET | Bitwise XOR |
| ~ | TOKEN_TILDE | Bitwise complement |
| << | TOKEN_LESS_LESS | Left shift |
| >> | TOKEN_GREATER_GREATER | Right shift |

The same token can have different grammatical roles in different contexts. For example, & is a token used for a reference type in the parser's type grammar; that does not mean every occurrence of ampersand is a reference expression.

## 5.12 Punctuation and delimiters

| Spelling | Token | Meaning in the lexical grammar |
|---|---|---|
| -> | TOKEN_ARROW | Arrow |
| => | TOKEN_FAT_ARROW | Fat arrow |
| . | TOKEN_DOT | Member/path punctuation |
| .. | TOKEN_DOT_DOT | Range punctuation |
| ..= | TOKEN_DOT_DOT_EQUAL | Inclusive range punctuation |
| ... | TOKEN_ELLIPSIS | Ellipsis |
| : | TOKEN_COLON | Type/label separator |
| :: | TOKEN_COLON_COLON | Path separator |
| ; | TOKEN_SEMICOLON | Statement separator/terminator where grammar uses it |
| , | TOKEN_COMMA | List separator |
| @ | TOKEN_AT | Attribute/annotation prefix in supported grammar |
| ? | TOKEN_QUESTION | Question-mark token |
| ( and ) | TOKEN_LPAREN, TOKEN_RPAREN | Parenthesized expressions and parameter lists |
| { and } | TOKEN_LBRACE, TOKEN_RBRACE | Blocks and brace-delimited constructs |
| [ and ] | TOKEN_LBRACKET, TOKEN_RBRACKET | Array/type/index delimiters |

### Ethiopic punctuation aliases

The scanner explicitly maps the following Ethiopic punctuation to the same token categories as ASCII punctuation:

| Ethiopic mark | Code point | Token category | ASCII equivalent |
|---|---:|---|---|
| ፥ | U+1365 | TOKEN_COLON | : |
| ። | U+1362 | TOKEN_SEMICOLON | ; |
| ፤ | U+1364 | TOKEN_SEMICOLON | ; |
| ፣ | U+1363 | TOKEN_COMMA | , |
| ፡ | U+1361 | whitespace (not a token) | space |

These are lexer aliases only. The parser decides where the resulting colon, semicolon, or comma token is legal.

## 5.13 The unknown-symbol rule

After handling recognized multi-character sequences, the scanner advances one Unicode code point and checks the single-character switch. If the code point is not in the switch and is not an identifier, numeral, whitespace, comment, or literal delimiter, it emits an unknown-token diagnostic and a TOKEN_ERROR.

This behavior is useful when debugging a file pasted from a rich-text editor. Smart punctuation, zero-width characters, emoji, or visually similar Unicode operators may look reasonable on screen but are not necessarily AKSUM syntax.

When an unexpected-token diagnostic appears:

1. Inspect the exact source bytes or code points around the reported location.
2. Replace suspicious punctuation with the exact ASCII or Ethiopic character listed in this chapter.
3. Save as UTF-8.
4. Run aksum check file.ኣክ again.
5. If the character should be supported, add a lexer regression test before changing the language manual.

## 5.14 Inspecting the real token stream

The C11 CLI advertises --dump-tokens. From the repository root, build the compiler and inspect a source file:

~~~sh
make -C c-compiler
./c-compiler/build/aksum build book/examples/return_geez.ኣክ --dump-tokens
~~~

The dump prints source location, token name, and lexeme. It answers “what did the lexer see?” It does not, by itself, prove that parsing, semantic analysis, code generation, linking, or execution succeeded.

Useful adjacent commands from the compiler's own usage text are:

~~~sh
./c-compiler/build/aksum version
./c-compiler/build/aksum check book/examples/return_geez.ኣክ
./c-compiler/build/aksum build book/examples/return_geez.ኣክ -o /tmp/ak-return
/tmp/ak-return
~~~

The book's verification script runs the shipped examples through the compiler. The compiler's C test suite remains a separate and broader test layer.

## 5.15 Lexical errors worth learning

| Mistake | Why it fails or surprises | Correction |
|---|---|---|
| Saving the file as a legacy code page | UTF-8 validation rejects malformed byte sequences | Save as UTF-8 |
| Typing a visually similar but unsupported symbol | It becomes an unknown token | Use a spelling from the operator/punctuation tables |
| Forgetting the closing double quote | Unterminated string diagnostic | Close the string |
| Forgetting */ | Unterminated block-comment diagnostic | Close the block comment |
| Using a nested block comment | Scanner has no nesting-depth counter | Avoid nesting or split comments |
| Writing 7. expecting a float | Decimal scanner requires a digit after the dot | Write 7.0 |
| Assuming exponent notation works | The shown decimal scanner does not consume an exponent | Verify a test before using it |
| Using Ge'ez digits as ordinary decimal digits | Ethiopic numerals use a separate numeral parser | Use ASCII decimal digits or valid Ethiopic numeral sequences |
| Using Ge'ez characters in a lifetime name | Lifetime scanner accepts ASCII name characters only | Use ASCII lifetime identifiers |

## 5.16 A Ge'ez-first complete program

The following is a deliberately small program. It uses the Ge'ez keyword spellings from the C11 keyword table, while retaining the conventional ASCII entry-point identifier main and type spelling int.

~~~aksum
ተግባር main(): int {
    ለውጥ ቁጥር: i64 = 40 + 2;
    ተመለስ ቁጥር - 42;
}
~~~

Its intended behavior is to return process status zero. The name ቁጥር is an identifier, not a reserved keyword in the lexer table. The words ተግባር, ለውጥ, and ተመለስ are reserved Ge'ez keyword spellings. The arithmetic expression deliberately avoids assumptions about output APIs.

This file is included in book/examples/return_geez.ኣክ. The automated verification job compiles and executes it. Its verification status is determined by the Actions run attached to the commit, not by the fact that the code appears in print.

## 5.17 Chapter summary

The AKSUM 3.0.1 C11 lexer is a UTF-8-aware scanner with an explicit keyword table, numeric scanners, string and character handling, lifetime tokens, ASCII operators, and selected Ethiopic punctuation aliases. The most important habits are:

- Treat source as UTF-8 bytes, not as an arbitrary local encoding.
- Distinguish Unicode code points from UTF-8 byte lengths.
- Use exact keyword spellings from the compiler's token table.
- Remember that the Ge'ez wordspace is whitespace, not punctuation.
- Distinguish lexer recognition from parser acceptance and semantic validity.
- Use --dump-tokens to inspect what the compiler actually recognized.
- Keep examples tied to compiler tests and a recorded release version.

### Implementation files for this chapter

- c-compiler/include/token.h
- c-compiler/include/utf8.h
- c-compiler/include/lexer.h
- c-compiler/src/token.c
- c-compiler/src/utf8.c
- c-compiler/src/lexer.c
- c-compiler/src/main.c
- c-compiler/tests/test_compiler.c
