# AKSUM Language Specification

- **Version**: `2.1.0` (**FROZEN**)
- **Backward Compatibility**: Preserves AKSUM `1.0` and `2.0` programs
- **Target ABI**: `x86_64-linux` (ELF64 System V AMD64)
- **File Extensions**: `.ak`, `.aksum`, `.አክ`

---

## 1. Lexical Grammar & Unicode Normalization

1. **Encoding**: Input files MUST be valid UTF-8. UTF-8 BOM (`EF BB BF`) at byte 0 is stripped. Lone UTF-16 surrogates, truncated sequences, overlong encodings, and invalid bytes are hard lexical errors (`STAGE_LEXER`).
2. **Unicode Normalization**: Source text is normalized to **Unicode NFC** before tokenization (`utf8.c`). Canonical equivalents (e.g., precomposed vs NFD combining marks) produce identical token lexemes and identifiers.
3. **Position Tracking**: Line numbers are 1-based (`\n` increments line); visual columns are 1-based codepoint offsets skipping Unicode combining marks (`U+135D..U+135F` and `Mn`/`Mc`/`Me` categories).
4. **Comments**:
   - Line comments: `// ...` through `\n` or EOF, and `/// ...` documentation comments.
   - Block comments: `/* ... */`.
5. **Identifiers**:
   - Start: ASCII `[A-Za-z_]`, Ge'ez syllabics (`U+1200..U+135C`, `U+2D80..U+2DDF`, `U+AB00..U+AB2F`), or non-ASCII alphabetic Unicode codepoints.
   - Continuation: Identifier-start characters, ASCII digits `[0-9]`, or combining marks.
6. **Literals**:
   - **Integers**: Decimal (`42`, `1_000`), hex (`0xFF_00`), binary (`0b1010_0101`), and Ethiopic numerals (`፩`..`፼`, `U+1369..U+137C`). Integer literals default to `i64` unless typed/inferred to `i8`/`i16`/`i32`/`u8`/`u16`/`u32`/`u64`/`usize`.
   - **Floats**: Decimal with fractional/exponent parts (`3.14`, `1.0e-5`), defaulting to `f64` (coercible to `f32`).
   - **Strings**: `"..."` with escapes (`\n`, `\r`, `\t`, `\\`, `\"`, `\0`, `\xHH`). UTF-8 byte-backed immutable runtime strings.
   - **Chars**: `'a'`, `'\n'`, `'ሀ'` representing a 32-bit Unicode scalar value (`char`).
   - **Booleans**: `true` / `እውነት`, `false` / `ሐሰት`.

## 2. Bilingual Keyword Equivalence

AKSUM supports one unified grammar with equivalent Ge'ez and English keywords. Both forms lower to identical AST nodes and semantics:

| Concept | Ge'ez | English |
|---------|-------|---------|
| Function | `ተግባር` | `func`, `fn` |
| Entry symbol | `ዋና` | `main` |
| Mutable binding | `ለውጥ` | `var` |
| Immutable constant | `ቋሚ` | `const` |
| Import | `ጨምር`, `አስገባ` | `import` |
| Return | `ተመለስ` | `return` |
| Defer | `አስተናግድ` | `defer` |
| Conditional | `ከሆነ` | `if` |
| Else | `ሌላ` | `else` |
| While loop | `እስከ` | `while` |
| For loop / In | `ለ` / `ውስጥ` | `for` / `in` |
| Switch / Case / Default | `ወደ` / `ጉዳይ` / `ነባሪ` | `switch` / `case` / `default` |
| Pattern Match | `አዛምድ` | `match` |
| Break / Continue | `ሰብስብ` / `ቀጥል` | `break` / `continue` |
| Struct / Enum | `መዋቅር` / `መረጃ` | `struct` / `enum` |
| Trait / Impl | `ባህሪ` / `ትግበራ` | `trait` / `impl` |
| Type cast / Type alias | `እንደ` / `አይነት` | `as` / `type` |
| Unsafe / Extern | `ያልተጠበቀ` / `ውጭ` | `unsafe` / `extern` |
| Inline / Async / Await | `ውስጠ_መስመር` / `ያልተመሳሰለ` / `ጠብቅ` | `inline` / `async` / `await` |
| Self receiver / Void | `ራሱ` / `ባዶ` | `self` / `void` |
| Booleans | `እውነት` / `ሐሰት` | `true` / `false` |

Ge'ez punctuation equivalents: `፡` (word separator), `።` / `፤` (`;`), `፣` (`,`), `፥` (`:`). Semicolons are optional where statement boundaries are unambiguous (e.g., at newlines/braces).

## 3. Grammar & Operator Precedence

### 3.1 Top-Level Declarations
- `import "std/<mod>";` or `import "<relpath>";` or `import "<pkg>";`
- `const NAME[: Type] = Expr;`
- `[@packed] [@repr(C)] struct Name[<T, ...>] { field: Type, ... }`
- `enum Name[<T, ...>] { UnitVar, TupleVar(Type, ...), ... }`
- `trait Name[<T>] { func sig(...); ... }`
- `impl [Trait for] Type[<T>] { func method(self, ...) { ... } }`
- `extern "C" { func c_fn(arg: Type, ...) [-> RetType]; ... }`
- `[@export[("name")]] [async|inline|unsafe|const] func name[<T: Bound>](params...) [:|-> RetType] Block`

Top-level `const` bindings are module-wide compile-time constants visible across all functions. Top-level `var` statements execute inside the synthesized script entry point (`aksum_entry`); cross-function mutable state is passed explicitly via references or raw/heap pointers (`*mut T`).

### 3.2 Operator Precedence (Lowest to Highest)
1. **Assignment**: `=`, `+=`, `-=`, `*=`, `/=`, `%=` (statement-level right-hand evaluation)
2. **Logical OR**: `||` (short-circuiting left-to-right)
3. **Logical AND**: `&&` (short-circuiting left-to-right)
4. **Bitwise OR**: `|`
5. **Bitwise XOR**: `^`
6. **Bitwise AND**: `&`
7. **Equality**: `==`, `!=`
8. **Relational / Ordering**: `<`, `<=`, `>`, `>=`
9. **Bit Shifts**: `<<`, `>>` (arithmetic on signed, logical on unsigned)
10. **Additive**: `+`, `-`
11. **Multiplicative**: `*`, `/`, `%`
12. **Type Cast**: `expr as Type`
13. **Prefix Unary**: `-`, `!`, `~`, `&`, `&mut`, `&raw`, `&raw mut`, `*` (deref in `unsafe`), `await`
14. **Postfix**: `call(args...)`, `arr[idx]`, `obj.member`, `tuple.0`, `.await`, `?` propagation where typed

### 3.3 Evaluation Order
- Function arguments, binary operands (`+`, `-`, `*`, etc.), array elements, and struct literal fields are evaluated strictly **left-to-right**.
- `&&` and `||` short-circuit: the right-hand operand is NOT evaluated if the left-hand operand determines the boolean result.

## 4. Module Visibility & Resolution
- Resolution search order: relative to importing file -> project `src/` -> `.aksum/pkgs/<pkg>/src/` -> `-I` search directories -> `--std-dir` (`std/*`).
- Circular module imports (`A -> B -> A`) are diagnosed and rejected at compile time.

## 5. Error & Trap Semantics
- Recoverable domain errors use `Result<T, E>` and `Option<T>`.
- Division or modulo by zero (`i / 0`, `i % 0`), out-of-bounds dynamic array indexing, invalid allocation requests, and runtime `panic()` traps invoke `__ak_rt_panic` and terminate the process with a non-zero exit code.
- Compilation errors stop code generation and exit non-zero with line/column diagnostics.
